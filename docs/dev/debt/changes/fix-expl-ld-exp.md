# libc

## change [expl, sinhl, coshl and tanhl]

- [sinhl, coshl and tanhl](../../../core/libs/prx/libc/src/Math.cpp) (libc) use FreeBSD 11.4 msun's ld80 `e_sinhl.c`, `e_coshl.c` and `s_tanhl.c` over [`s_expl.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/ld80/s_expl.c) and `k_expl.h` at the caller's x87 precision. The original port matched that host build on 30 million inputs at 64 bits and 5 million at 53 bits. Following the [PPSA02681 and PPSA26344 module readings](https://github.com/boykopovar/AnyPS5/issues/22838#issuecomment-7467697233), `sinhl` returns x unchanged below magnitude 2^-33 and raises `FE_INEXACT` at that boundary. Both `sinhl` and `coshl` set `ERANGE` on finite overflow. The last finite input magnitude is derived from 16385 × ln 2. That exact cutoff is unmeasured on console. Their polynomials and `tanhl` still differ from the [bundled library](https://github.com/boykopovar/AnyPS5/issues/22838).

## change [expm1l]

- [expm1l](../../../core/libs/prx/libc/src/MathExact.cpp) (libc) follows the `libc.prx` bundled with PPSA10122 01.101.000 (0x474c0): an argument within ±2^-66 is returned, below -ln 2 and from ln 5 up the result is `expl(x) - 1`, and between those a rational approximation is evaluated at `x`, `x - ln 2` or `x - 2 ln 2`. Overflow, and the underflow of the inner `expl` for a large negative argument, set `errno` to `ERANGE` as that code does. 500,000 arguments, a fifth of them raw 80-bit patterns, give the same bits, exception flags and `errno` as that code run natively on Windows at 64-, 53- and 24-bit precision and at 64-bit precision in each rounding direction. Other SDK versions and the system `libSceLibcInternal` are not compared

## add Functional

- [expl](../../../core/libs/prx/libc/src/MathExact.cpp) (libc) is the wrapper the `libc.prx` bundled with PPSA10122 01.101.000 has at 0x47430: a zero gives 1, an infinity gives itself or `+0`, a NaN is returned unchanged, and any other argument goes through `_LExp` with a factor of 1 and no scaling, which sets `errno` to `ERANGE` on overflow and underflow. 300,000 arguments give the same bits, exception flags and `errno` as that code run natively on Windows at 64-, 53- and 24-bit precision, and at 64-bit precision in each rounding direction. An argument with a nonzero exponent and a clear integer bit, which the x87 never produces, raises only `FE_INVALID` at 53- and 24-bit precision where that code also raises `FE_INEXACT`. Other SDK versions and the system `libSceLibcInternal` are not compared
