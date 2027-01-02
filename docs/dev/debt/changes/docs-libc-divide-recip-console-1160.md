# libc

## change [_Divide, _FDivide, _Recip and _FRecip]

- [_Divide, _FDivide, _Recip and _FRecip](../../../core/libs/prx/libc/src/DinkumwareInternals.cpp) (libc) - a title process and a title's own `libc.prx` are not measured on a console. The functions divide with the host's IEEE-754 division. In a PS5 payload process (firmware 11.60, one run) the system `libSceLibcInternal` gave the same bits for 94 calls as this code does with DAZ and FTZ set (MXCSR 0x9fc0), and the same invalid, divide-by-zero, overflow, underflow and inexact flags for the 44 that recorded them. They cover signed zeros, infinities, overflow, underflow, quiet NaNs, signaling NaNs (returned quieted, with invalid) and 1/3 in the three directed rounding modes. `_Recip` of a subnormal then gives infinity with divide-by-zero, and `_Recip(1e308)` gives zero
