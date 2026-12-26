# libSceLibcInternal

## add Functional

- [num_get bool and field members, num_put<char>::_Put and _Rep](../../../core/libs/prx/libSceLibcInternal/NumGet.cpp) (libSceLibcInternal) - `do_get(bool&)`, `_Getifld` and `_Getffldx` of `num_get<char>` and `num_get<wchar_t>` and `_Put` and `_Rep` of `num_put<char>` follow [Microsoft STL xlocnum](https://github.com/microsoft/STL/blob/770da5aa457af11f0a796600e1aa6f7f6fce14a6/stl/inc/xlocnum) and are not compared with a console. `_Getifld` and `_Getffldx` read their guest iterators and locale directly, as the merged `_Getffld` does, and throw on null arguments.
