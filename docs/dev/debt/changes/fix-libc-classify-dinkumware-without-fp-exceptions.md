# libc

## add Functional

- [_Dclass, _FDclass](../../../core/libs/prx/libc/src/MathExact.cpp) and [__fpclassifyd](../../../core/libs/prx/libc/include/SonyCrt.hpp) (libc, also libSceAmpr) classify binary64 and binary32 by integer exponent and fraction fields without changing errno or floating-point exception flags, including signaling NaNs and subnormals, returning the Dinkumware codes of [xdtest.c](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/xdtest.c) and [xfdtest.c](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/xfdtest.c). On a PS5 payload (firmware 11.60, two runs; a title process may differ; prototypes assumed) the console's `libSceLibcInternal` returned the same codes (-1, -2, 0, 1, 2) for 12, 12 and 10 inputs, with errno 0 and no flags raised, at MXCSR 0x9fc0 and 0x1f80; signaling NaNs were not run. Title imports: `__fpclassifyd` 2 of 56, the other two none.
