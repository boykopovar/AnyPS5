# libc

## change [exp2]

- [exp2](../../../core/libs/prx/libc/src/Math.cpp) (libc) has sampled double inputs. It is FreeBSD msun's [`s_exp2.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/s_exp2.c) with `twom1000` read at run time. Unlike FreeBSD, and as the titles' `libc.prx` does, it sets `ERANGE` in msun's overflow (`x >= 1024`) and underflow (`x <= -1075`) branches. On overflow and deep underflow, the x87 and MXCSR flags match samples from PPSA26344 and PPSA28050. Unmasked exceptions are untested. It gives the same bits and `errno` as the `exp2` bundled with PPSA07923 and PPSA05916 on 320 million random and 44,624 structured arguments on a Windows host; the FMA-contracted build bundled with PPSA13934 differs on 30,671 of the random ones.

## change [exp2f]

- [exp2f](../../../core/libs/prx/libc/src/Math.cpp) (libc) is FreeBSD msun's [`s_exp2f.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/s_exp2f.c), with `twom100` read at run time and `x + redux` rounded to float, as msun's `volatile` reads and `STRICT_ASSIGN` do. As in the `libc.prx` that titles ship, `errno` is set to `ERANGE` only in msun's overflow (`x >= 128`) and underflow (`x <= -150`) branches, so a subnormal result leaves it unchanged. On overflow and deep underflow, the x87 and MXCSR flags match samples from PPSA26344 and PPSA28050. Unmasked exceptions are untested. It gives the same bits and `errno` as the `exp2f` of the `libc.prx` bundled with PPSA07923, PPSA05916 and PPSA13934 for all 2^32 arguments, run on a Windows host.

## add Functional

- [sqrt, sqrtf, atanhf, lgamma and lgammaf](../../../core/libs/prx/libc/src/Math.cpp) (libc) use the guest error helper for negative square roots, `atanhf` domain errors and poles, and log-gamma poles. Tests compare x87 and MXCSR separately against the libraries bundled with PPSA26344 and PPSA28050. A signaling NaN passed to square root raises invalid in MXCSR alone. The comparison covers masked exceptions and samples of inputs. Firmware libraries and traps remain unverified.
