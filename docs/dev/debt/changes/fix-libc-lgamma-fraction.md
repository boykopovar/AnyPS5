# libc

## change [lgamma and signgam]

- [lgamma and signgam](../../../core/libs/prx/libc/src/Math.cpp) (libc) - For ±2^-1074 a PS5 12.70 payload at MXCSR 0x9fc0 gave 0x40875427f6acad6f (746.52), here −log(|x|) gives 744.44. Console 0x1f80 is unmeasured. Based on FreeBSD 11.4 `e_lgamma_r.c`, `lgamma` sets `ERANGE` at poles (zero and negative integers), leaves it unset on overflow at 1e308 and recovers false poles from quarter or half fractions at magnitudes ≥2^50. PPSA26344 and PPSA28050 give finite values there in all rounding modes, with some low bits different. Earlier checks used PPSA08194 and 54 other non-FMA builds. FMA differed on about 15%. `signgam` (`5gOOC0kzW0c`, initially 0 per [FreeBSD](https://github.com/freebsd/freebsd-src/blob/stable/11/lib/msun/src/s_signgam.c)) is −1 for negative nonintegers with odd floor, +1 otherwise including −0 (−1 upstream) and poles, as measured on PS5. PPSA99004 imports `lgamma`.
