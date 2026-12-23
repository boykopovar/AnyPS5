# libSceLibcInternal

## add Functional

- [_Quad and _Quadph non-finite arguments](../../../core/libs/prx/libSceLibcInternal/Quad.cpp) (libSceLibcInternal) - not measured on the console. A NaN or infinite argument gives a NaN remainder and quadrant 0, or 0x80000000 when `retcode & 1`: in [xxxquad.h](https://github.com/bergsteiger/realwork/blob/19b446ce8ad2adf82ab8ce7988bc003221accad2/common/components/rtl/external/Embarcadero/DelphiBerlin/cpprtl/Source/dinkumware64/source/xxxquad.h) an infinity becomes a NaN at its first subtraction, every later step keeps the NaN, and the quadrant is an `int` or `long` conversion of it, which is the lowest value on x86. A NaN or infinite phase adds no quadrant to `_Quadph` and makes its remainder NaN. The NaN's sign and payload and `FE_INVALID` are not reproduced. Closes when: measured on the module.
