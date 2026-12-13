# libc

## change [exp]

- [exp](../../../core/libs/prx/libc/src/Math.cpp) (libc) - Directed results and some subnormal flags still differ from the PPSA26344 and PPSA28050 modules. Unmasked exceptions are unverified. This is FreeBSD msun's [`e_exp.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/e_exp.c) with the titles' correctly rounded `exp(1)` and range reporting. Tiny arguments return `1 + x`, which can be exact. Earlier Windows samples matched the bits and `errno` of PPSA07923 and PPSA05916 on 320 million random arguments. The FMA-contracted PPSA13934 build differed on 44,911.

## change [cosh]

- [cosh](../../../core/libs/prx/libc/src/Math.cpp) (libc) - Sampled result bits still differ from PPSA26344 and PPSA28050. Unmasked exceptions are unverified. The implementation uses fdlibm's [`e_cosh.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/e_cosh.c) through this file's `expm1` and `exp`, including the `exp(|x|/2)` product near overflow. Earlier Windows samples matched PPSA07923 and PPSA05916 bits and `errno` on 300,000 random and 400,000 threshold inputs. The FMA-contracted PPSA13934 copy differed by one unit in the last place on 78 random and 162 threshold arguments.

## change [erf and erfc]

- [erf and erfc](../../../core/libs/prx/libc/src/Math.cpp) (libc) - Sampled results and some `erfc` underflow flags differ from PPSA26344 and PPSA28050. Sampled `erfcf` results differ as well. Unmasked exceptions are unverified. Both follow FreeBSD msun's [`s_erf.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/s_erf.c) over this file's `exp`. The `erfc` cutoff at 28 follows PPSA08194. Earlier Windows samples matched PPSA07923 and PPSA05916 bits and `errno` on 16 million random and 116,217 structured arguments each. The FMA-contracted PPSA13934 build differed on 661,846 results.

## change [sinh]

- [sinh](../../../core/libs/prx/libc/src/Math.cpp) (libc) - Bundled copies differ on directed results. Unmasked exceptions and the system `libSceLibcInternal` are unverified. This follows the PPSA08194 copy of FreeBSD msun's [`e_sinh.c` at release/9.0.0](https://github.com/freebsd/freebsd-src/blob/release/9.0.0/lib/msun/src/e_sinh.c) over this file's `Expm1` and `exp`. Earlier native comparisons matched PPSA08194 bits, `errno` and flags on 300,012 arguments. FMA builds including PPSA34008 differed on about 33 through their own `exp` and `expm1`.
