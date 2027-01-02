# libc

## change [atanf]

- [atanf](../../../core/libs/prx/libc/src/Math.cpp) (libc) - unmasked exceptions and directed rounding outside the samples from PPSA26344 and PPSA28050 are unverified. Based on FreeBSD msun's [`s_atanf.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/s_atanf.c). The earlier Windows comparison with the `libc.prx` of PPSA07923, PPSA05916 and PPSA13934 covered all 2^32 arguments for result bits and `errno` only. The [PS5 sample](https://github.com/boykopovar/AnyPS5/pull/30727#issuecomment-8092098585) covers 23 calls in a firmware 11.60 payload with the system library, default rounding and masked exceptions. It does not record MXCSR or cover a title process.

## change [atan2f]

- [atan2f](../../../core/libs/prx/libc/src/Math.cpp) (libc) - unmasked exceptions and directed rounding outside the sampled pairs from PPSA26344 and PPSA28050 are unverified. Based on FreeBSD msun's [`e_atan2f.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/e_atan2f.c). The earlier Windows comparison with the `libc.prx` of PPSA07923, PPSA05916 and PPSA13934 covered result bits and `errno` for 200,001,024 pairs. The [PS5 sample](https://github.com/boykopovar/AnyPS5/pull/30727#issuecomment-8092098585) covers 102 calls in a firmware 11.60 payload with the system library, default rounding and masked exceptions. It does not record MXCSR or cover a title process.
