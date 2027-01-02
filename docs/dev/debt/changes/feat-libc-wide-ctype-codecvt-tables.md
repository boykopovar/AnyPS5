# libc

## change [codecvt<wchar_t,char,_Mbstatet> vtable]

- [codecvt<wchar_t,char,_Mbstatet> vtable](../../../core/libs/prx/libc/src/WideCodecvtFacet.cpp) (libc, NID `H-TDszhsYuY`) is thirteen `uintptr_t` slots, the `st_size` 104 of title `libc.prx` from PPSA26344 and of `libSceLibcInternal.sprx`. Slots 2 to 5 destroy, delete, retain and release a facet and the seven conversion virtuals follow [microsoft/STL xlocale](https://github.com/microsoft/STL/blob/7581ffdf333eb8d85f5daf254687a0cc332f9336/stl/inc/xlocale), shared with the libSceLibcInternal exports. `do_max_length` and `do_encoding` read the first word of the `_Cvtvec` at 0x0c of the facet, as the versioned `codecvt` of the PPSA03671 `libc.prx` does; the unversioned facet's layout is assumed to be the same. `_Getcvt` gives 1 for that word, so a facet filled from it answers 1 and 1. Offset-to-top and typeinfo remain zero, unlike the console's relocated entries. Not compared with a console.

## change [ctype<wchar_t> vtable]

- [ctype<wchar_t> vtable](../../../core/libs/prx/libc/src/WideCtypeFacet.cpp) (libc, NID `qdHsu+gIxRo`) is eighteen `uintptr_t` slots, the `st_size` 144 of the title `libc.prx` from PPSA16833. Slots 2 to 5 destroy, delete, retain and release a facet and slots 6 to 17 are the twelve `do_*` virtuals the libSceLibcInternal exports use. Offset-to-top and typeinfo remain zero, unlike the console's relocated entries. Destroying a facet does not free its character tables, and `do_toupper` reads an uppercase map from 0x20 of the facet, which this library's `_Getctype` does not supply, so a title that fills its facet from `_Getctype` may not reach a valid map. Not compared with a console.
