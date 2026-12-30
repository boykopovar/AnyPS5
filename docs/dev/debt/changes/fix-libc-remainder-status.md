# libc

## change [remainder, remainderf, remquo and remquof]

- [remainder, remainderf, remquo and remquof](../../../core/libs/prx/libc/src/Math.cpp) (libc) - NaN quotient bits come from `fprem1` C0/C3/C1, undefined by Intel and CPU dependent. The loop follows FreeBSD 11.4 [`e_remainder.S`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/amd64/e_remainder.S) and [`s_remquo.S`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/amd64/s_remquo.S). On Windows eleven title libraries matched bits, quotients and `errno` on 4,000,196 pairs per function. Zero divisors and infinite dividends set `EDOM` unless either input is NaN. PPSA26344 and PPSA28050 test the divisor under MXCSR for `remainder` and `remainderf`, then use the original operands for `fprem1`. With DAZ a subnormal divisor can give a finite result with invalid and `EDOM`. For subnormals and signaling NaNs, `remainderf` follows PPSA26344 where MXCSR differs. `remquo` flags remain unverified.
