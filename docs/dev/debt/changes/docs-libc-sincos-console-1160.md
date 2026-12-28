# libc

## change [sincos]

- [sincos](../../../core/libs/prx/libc/src/Math.cpp) (libc) - Title processes, bundled libraries on console and FMA builds remain unverified. A PS5 11.60 payload run matched system `libSceLibcInternal` on bits, `errno` and flags for 13 inputs at MXCSR 0x9fc0 (DAZ and FTZ). This follows FreeBSD msun [`s_sincos.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/s_sincos.c) with shared `sin` and `cos` reduction and kernels, checked against upstream without FMA. In PPSA07923 and PPSA05916, `sincos` [matched](https://github.com/boykopovar/AnyPS5/pull/16740#issuecomment-6718722071) their own `sin` and `cos` on bits and `errno` for 300,000 inputs each. Unlike upstream, this sets `EDOM` on the same arguments as `sin` and `cos`. PPSA26344 and PPSA28050 also set invalid in MXCSR and x87 status there.

## change [sin, cos and tan]

- [sin, cos and tan](../../../core/libs/prx/libc/src/Math.cpp) (libc) - Console flags for `tan` remain unverified. One PS5 11.60 payload run matched system `libSceLibcInternal` on bits and flags for 13 `sin` and `cos` inputs with DAZ and FTZ (MXCSR 0x9fc0). These follow FreeBSD msun [`s_sin.c`, `s_cos.c` and `s_tan.c`](https://github.com/freebsd/freebsd-src/tree/release/11.4.0/lib/msun/src). As in title `libc.prx`, the high words `0x7ff00000` and `0xfff00000` (infinities and some NaNs) set `EDOM`. Other NaNs preserve `errno`. PPSA26344 and PPSA28050 raise invalid in MXCSR and x87 on that domain path. Some directed finite results differ. On Windows, bits matched PPSA07923 and PPSA05916 on 320 million random and 69,316 structured inputs. PPSA13934 with FMA differed on about 0.35% (`sin`, `cos`) and 0.7% (`tan`) of random inputs.
