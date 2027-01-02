# libc

## add Functional

- [Dinkumware single-precision decimal conversion](../../../core/libs/prx/libc/src/DinkumwareInternals.cpp) (libc) - other SDK versions, non-C locales and console execution remain unverified. In the PPSA28050 and PPSA26344 modules, the nine-digit coefficient rounds up for any nonzero discarded tail in `_Stof` and `_Stofx`, and for a first discarded digit of at least five in `_WStof`. The exponent stops accumulating beyond 99,999,999 and combines with the caller scale modulo 2^64.
