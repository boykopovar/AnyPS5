# libc

## change [fmod and fmodf]

- [fmod and fmodf](../../../core/libs/prx/libc/src/Math.cpp) (libc) - `fmod` takes its finite results and exception flags from the host `std::fmod`, while `fmodf` uses FreeBSD 11.4 [`e_fmodf.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/e_fmodf.c); neither function's exception flags were compared with the console. They set `EDOM` exactly where FreeBSD 11.4 [`e_fmod.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/e_fmod.c) returns `(x*y)/(x*y)`: a zero divisor, an infinite or NaN dividend, or a NaN divisor. There a NaN divisor is returned quieted, then a NaN dividend, then the default NaN. For `fmod`, the `libc.prx` bundled with eleven titles (PPSA04158 to PPSA35169) gives the same bits and `errno` on 4,000,256 sampled pairs on a Windows host; the updated `fmodf` finite path was not re-compared against those modules.
