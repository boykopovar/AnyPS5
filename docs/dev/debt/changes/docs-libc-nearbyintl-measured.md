# libc

## change [nearbyintl]

- [nearbyintl](../../../core/libs/prx/libc/src/Math.cpp) (libc) - uses host `nearbyint`. A PS5 payload process (firmware 11.60) raised no `FE_INEXACT`, `FE_INVALID` or other flag for 23 inputs of the 80-bit x87 format in round-to-nearest: halves rounded to even, a signaling NaN came back quiet with its payload and sign kept, and denormals became signed zero. A MinGW `long double` run of host `nearbyint` over 15 of those bit patterns raised no flag either and returned the same values. Other rounding modes, `errno`, a title process and hosts other than MinGW were not measured.
