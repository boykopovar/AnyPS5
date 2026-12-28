# libc

## change [pow]

- [pow](../../../core/libs/prx/libc/src/Math.cpp) (libc) - Low bits and exception flags near rounded underflow can differ from PPSA26344 and PPSA28050. A one-bit change before the guest x87 scaler can change exactness on conversion to double. Tests sample inputs with masked exceptions. FreeBSD msun [`e_pow.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/e_pow.c) here uses the earlier fdlibm rules found in title libraries. `pow(1, y)` and `pow(-1, ±inf)` return NaN for NaN or infinite `y`. A negative base and noninteger exponent set `EDOM`. Only final overflow and underflow set `ERANGE`, excluding the huge-exponent and zero-base shortcuts. Earlier Windows checks matched PPSA07923 and PPSA05916 on bits and `errno` for 320 million random and 2,916 special pairs. PPSA13934 with FMA differed on 85,862 random pairs.
