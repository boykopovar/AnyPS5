# libc

## change [expm1f]

- [expm1f](../../../core/libs/prx/libc/src/Math.cpp) (libc) is FreeBSD msun's [`s_expm1f.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/s_expm1f.c) (`Expm1f`, shared with `tanhf`). For finite inputs starting at 0x42b17218, PPSA26344 and PPSA28050 return positive infinity, even rounding down or toward zero. They set `ERANGE` and raise overflow and inexact in MXCSR and x87. Large negative inputs leave `errno` unchanged. The comparison covers masked exceptions. The earlier Windows comparison with PPSA07923 and PPSA05916 matched bits and `errno` for all 2^32 arguments. The FMA-contracted build bundled with PPSA13934 differs by 1 ulp on 197,464 arguments.

## change [sinhf]

- [sinhf](../../../core/libs/prx/libc/src/Math.cpp) (libc) follows PPSA28319 (FreeBSD msun's [`e_sinhf.c`](https://github.com/freebsd/freebsd-src/blob/5aa554c7e5b6fd9042986df07f12ac5687e41392/lib/msun/src/e_sinhf.c) before `__ldexp_expf`) and squares `expf(|x| / 2)` between `logf(FLT_MAX)` and the overflow threshold, calling msun's [`expm1f`](https://github.com/freebsd/freebsd-src/blob/59bc2f095289a10b8cfa55cbb2b45c3bd6c2d4ae/lib/msun/src/s_expm1f.c) and [`expf`](https://github.com/freebsd/freebsd-src/blob/59bc2f095289a10b8cfa55cbb2b45c3bd6c2d4ae/lib/msun/src/e_expf.c). The earlier Windows check matched through the threshold. On overflow, PPSA26344 and PPSA28050 raise overflow and inexact in MXCSR and x87 and set `ERANGE` before `x * 1e37`. At 0x42b2d4fc rounding up, this code returns 0x7f7fffec and both return 0x7f7fffef. Traps and firmware `libSceLibcInternal` (Ruffle PPSA68091, RetroArch PPSA99169) remain untested.
