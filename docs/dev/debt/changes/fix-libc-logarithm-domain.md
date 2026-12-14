# libc

## change [log]

- [log](../../../core/libs/prx/libc/src/Math.cpp) (libc) has sampled double inputs and no check of unmasked exceptions. For either zero, the bundled libraries from PPSA26344 and PPSA28050 set the divide-by-zero flag in MXCSR and x87. It is FreeBSD msun's [`e_log.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/e_log.c). As the titles' `libc.prx` does, it sets `ERANGE` for ±0 and `EDOM` for every nonzero argument with the sign bit set (negatives, `-inf` and negative NaNs), which are exactly msun's two error returns. It gives the same bits, NaN payloads included, and `errno` as the `log` bundled with PPSA07923 and PPSA05916 on 320 million random and 20,159 structured arguments on a Windows host. The FMA-contracted build bundled with PPSA13934 differs on 262,780 of the random ones.

## change [logf]

- [logf](../../../core/libs/prx/libc/src/Math.cpp) (libc) is FreeBSD msun's [`e_logf.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/e_logf.c), with `vzero` read at run time as msun's `volatile` read does. As in the `libc.prx` that titles ship, `errno` is set to `ERANGE` for ±0 and to `EDOM` for every nonzero argument with the sign bit set, negative NaNs and -inf included. Positive NaNs and +inf leave it unchanged. The divide-by-zero flags in MXCSR and x87 match the bundled libraries from PPSA26344 and PPSA28050 at either zero. Other flags and unmasked exceptions are outside this comparison. Its bits and `errno` match the `logf` of the `libc.prx` bundled with PPSA07923 and PPSA05916 for all 2^32 arguments, run on a Windows host. The FMA-contracted build bundled with PPSA13934 differs from it by 1 ulp on 961,881 arguments, so no single port matches every title's last bit.

## change [log1pf]

- [log1pf](../../../core/libs/prx/libc/src/Math.cpp) (libc) is unverified for unmasked exceptions, other FMA variants and firmware `libSceLibcInternal`. It follows FreeBSD msun's [`s_log1pf.c`](https://github.com/freebsd/freebsd-src/blob/59bc2f095289a10b8cfa55cbb2b45c3bd6c2d4ae/lib/msun/src/s_log1pf.c) for all finite inputs above -1, with identical bits on that domain. The bundled libraries from PPSA26344 and PPSA28050 return negative infinity at -1 without changing flags or `errno`. Inputs below -1 and negative NaNs raise invalid in MXCSR and x87 and set `EDOM`. A positive signaling NaN raises invalid in MXCSR alone. Issue [#9707](https://github.com/boykopovar/AnyPS5/issues/9707) measured about 1.4 million result-bit differences against a Windows host implementation in 20 million samples.
