# libc

## change [frexp]

- [frexp](../../../core/libs/prx/libc/src/Math.cpp) (libc) - a title process, a title's own `libc.prx` on a console, unmasked traps and other SDK versions are unverified. In a PS5 payload process (firmware 11.60, one run) the system `libSceLibcInternal` gave the same mantissa, exponent, `errno` and inexact, invalid and overflow flags for 23 inputs as this code does with DAZ and FTZ set (MXCSR 0x9fc0); a subnormal input then gives ±0.5 and the exponent -1076. The code follows the two bundled PPSA03766/PPSA07923 functions: exponent-bit decomposition, conditional double-precision subnormal scaling, zero exponent for zero/NaN/infinity, and unchanged signaling NaNs. Masked-exception observations cover rounding, DAZ/FTZ and sticky flags.

## change [frexpf]

- [frexpf](../../../core/libs/prx/libc/src/Math.cpp) (libc) - a title process, a title's own `libc.prx` on a console, unmasked traps and other SDK versions are unverified. In a PS5 payload process (firmware 11.60, one run) the system `libSceLibcInternal` gave the same mantissa, exponent, `errno` and inexact, invalid and overflow flags for 23 inputs as this code does with DAZ and FTZ set (MXCSR 0x9fc0); a subnormal input then gives ±0.5 and the exponent -151. It raised no overflow or inexact for large finite inputs, as the bundled PPSA03766 implementation this code follows: exponent-bit decomposition, conditional single-precision subnormal scaling, zero exponent for zero/NaN/infinity, and unchanged signaling NaNs. PPSA07923 agrees on results/exponents but unconditionally scales finite inputs, additionally raising overflow/inexact on large values; that SDK variant is not reproduced. Masked-exception observations cover rounding, DAZ/FTZ and sticky flags.

## change [modf and modff]

- [modf and modff](../../../core/libs/prx/libc/src/Math.cpp) (libc) - a title process, a title's own `libc.prx` on a console and unmasked exceptions are unverified. In a PS5 payload process (firmware 11.60, one run) the system `libSceLibcInternal` gave the same fraction, integral part, `errno` and inexact and invalid flags as this code for 23 inputs to each function. Linux comparisons with bundled libraries from PPSA03766 and PPSA07923 cover result and integral bits, errno, SSE/x87 flags and control state. Signaling NaNs retain their payload and quiet bit; the float path raises SSE invalid while the double path leaves flags unchanged, on that console too.
