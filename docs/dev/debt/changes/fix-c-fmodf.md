# libc

## change [fmod and fmodf]

- [fmod and fmodf](../../../core/libs/prx/libc/src/Math.cpp) (libc) - Console flags remain unverified. `fmod` uses integer shifts and remainders for finite inputs, `fmodf` FreeBSD 11.4 [`e_fmodf.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/e_fmodf.c). Both set `EDOM` where [`e_fmod.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/e_fmod.c) returns `(x*y)/(x*y)` for a zero divisor, infinite dividend or either NaN. They prefer the quieted divisor NaN, then dividend NaN, then default NaN. The previous host `fmod` matched eleven bundled libraries (PPSA04158 to PPSA35169) on bits and `errno` for 4,000,256 pairs on Windows. The new finite paths lack that full comparison. On Linux, `fmod` matched PPSA26344 and PPSA28050 on bits, `errno`, MXCSR and x87 flags for 51,936 calls each.
