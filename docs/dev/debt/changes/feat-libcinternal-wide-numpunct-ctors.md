# libSceLibcInternal

## remove `H+T2VJ91dds`

## remove `s1EM2NdPf0Y`

## remove `XOgjMgZ3fjo`

## remove `m4kEqv7eGVY`

## remove `MQJQCxbLfM0`

## remove `ElKI+ReiehU`

## remove `VHBnRBxBg5E`

## remove `lzK3uL1rWJY`

## remove `XDm4jTtoEbo`

## remove `uiRALKOdAZk`

## add Functional

- [numpunct<wchar_t> construction and destruction](../../../core/libs/prx/libSceLibcInternal/WideNumpunctConstruction.cpp) (libSceLibcInternal, NIDs `H+T2VJ91dds`, `s1EM2NdPf0Y`, `XOgjMgZ3fjo`, `m4kEqv7eGVY`, `MQJQCxbLfM0`, `ElKI+ReiehU`, `VHBnRBxBg5E`, `lzK3uL1rWJY`, `XDm4jTtoEbo`, `uiRALKOdAZk`): the console module was not read and no title was seen calling these. They mirror the implemented `numpunct<char>` forms: the strings are allocated with `operator new[]` and freed by the destructors and by the destructor slots of `_ZTVSt8numpunctIwE` in libc, the separators come from `localeconv` or are `.` and `,` for the default form (the `"C"` thousands separator is 0 except in the `(size_t)` and default forms, as for `char`), and the names are `false` and `true`. Named locales are those libc's `_Locinfo` accepts. A null object or `_Locinfo` is a guest fault.
