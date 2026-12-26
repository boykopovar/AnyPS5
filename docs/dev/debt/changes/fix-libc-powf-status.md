# libc

## change [powf]

- [powf](../../../core/libs/prx/libc/src/Math.cpp) (libc) - directed rounding and flags for tiny intermediates still differ from the PPSA26344 and PPSA28050 builds. Unmasked exceptions are unverified. The implementation uses the non-contracted arithmetic of FreeBSD msun's [`e_powf.c`](https://github.com/freebsd/freebsd-src/blob/release/9.0.0/lib/msun/src/e_powf.c). The previous Windows comparison on 100M pairs matched the result bits and `errno` of PPSA07923 and PPSA05916. The FMA-contracted build in PPSA13934 differed by one ulp on 26,405 pairs. The [PS5 sample](https://github.com/boykopovar/AnyPS5/pull/30729#issuecomment-8092099819) covers 529 calls in a firmware 11.60 payload with the system library, default rounding and masked exceptions. It does not record MXCSR or cover a title process.
