# libc

## change [strtof and wcstof](../../../core/libs/prx/libc/src/Strings.cpp) (libc) round to the nearest float

- [strtof and wcstof](../../../core/libs/prx/libc/src/Strings.cpp) (libc) round to the nearest float, where the console's `_Stof` in `libSceLibcInternal.sprx` (0x734a0) does not always: about a third of decimal inputs within a relative 2^-51 of a point halfway between two floats, and some hexadecimal inputs with more than 24 significant bits, come out one unit apart in the last place (`1e-40` is `0x1.16c3p-133` there and `0x1.16c2p-133` here). The console's own rounding is not reproduced; in a payload process on firmware 11.60 (two runs; a title process may differ; prototypes assumed) the console's `strtof` also left `errno` alone for the nonzero subnormals `1e-40`, `1.4e-45` and `-1e-40` under MXCSR 0x1f80, where this port sets `ERANGE` when inexact as the `libc.prx` does, and set it with a result of 0 under the process's own 0x9fc0.
