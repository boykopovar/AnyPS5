# libc

## change [num_get<wchar_t> vtable]

- [num_get<char> and num_get<wchar_t> vtables](../../../core/libs/prx/libc/src/NumGetFacet.cpp) (libc, NIDs `KfcTPbeaOqg` and `Y9C9GeKyZ3A`) are seventeen `uintptr_t` slots, the `st_size` 136 both have in the console's `libSceLibcInternal.sprx`. Slots 2 to 5 destroy, delete, retain and release a facet and slots 6 to 16 are the eleven `do_get` of [microsoft/STL xlocnum](https://github.com/microsoft/STL/blob/770da5aa457af11f0a796600e1aa6f7f6fce14a6/stl/inc/xlocnum) in its declaration order, so facet calls through the exported objects work and the libSceLibcInternal `num_get` exports use the same two tables. Offset-to-top and typeinfo remain zero, unlike the console's relocated entries. In a locale without a `numpunct` facet `do_get(bool&)` reads the C names `false` and `true`. The slot order and results were not compared with a console.

## change [num_get<char>::id, time_get<char>::id and the num_get<char> vtable]

- [num_get<char>::id and time_get<char>::id](../../../core/libs/prx/libc/src/LocaleSupport.cpp) (libc) are data objects that start at zero, as the public SDK's libSceLibcInternal table declares them and as the other facet ids are kept. libSceAmpr exported both and the `num_get<char>` vtable as throwing functions, which a data consumer reads as code; its qualified imports fall back to libc.
