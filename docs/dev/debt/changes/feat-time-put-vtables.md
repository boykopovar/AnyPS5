# libc

## change [time_put<char> vtable]

- [time_put<char> vtable](../../../core/libs/prx/libc/src/LocaleSupport.cpp) (libc, NID `OwfBD-2nhJQ`) has seven slots, matching `st_size` 56 on the title `libc.prx` from PPSA26344; their order follows microsoft/STL's declarations and is not measured. The destructor, `_Incref`, `_Decref` and `do_put` slots hold the functions of the facet `_Getcat` builds, so `do_put` formats through this library's `strftime`, not the facet's names. The destructor slots release no names (Dinkumware's facet frees them through `_Timevec`; the console's destructor is unverified), and the offset-to-top and typeinfo slots are zero, so `typeid` and `dynamic_cast` on such a facet do not work.

## change [time_put<wchar_t> vtable]

- [time_put<wchar_t> vtable](../../../core/libs/prx/libc/src/LocaleSupport.cpp) (libc, NID `5KOPB+1eEfs`) has seven slots, matching `st_size` 56 on the title `libc.prx` from PPSA26344; their order follows microsoft/STL's declarations and is not measured. The destructor, `_Incref`, `_Decref` and `do_put` slots hold the functions of the facet `_Getcat` builds, so `do_put` formats through this library's `wcsftime`, not the facet's names. The destructor slots release no names (Dinkumware's facet frees them through `_Timevec`; the console's destructor is unverified), and the offset-to-top and typeinfo slots are zero, so `typeid` and `dynamic_cast` on such a facet do not work.

## add Functional

- [collate<wchar_t> vtable](../../../core/libs/prx/libc/src/LocaleSupport.cpp) (libc, NID `rZwUkaQ02J4`) has nine slots in the order of microsoft/STL's and Dinkumware's declarations; its size is not measured. `do_compare`, `do_transform` and `do_hash` are the C-locale functions of the facet `_Getcat` builds and ignore the facet's own data. The offset-to-top and typeinfo slots are zero, so `typeid` and `dynamic_cast` on a facet built on it do not work.
- [numpunct<wchar_t> vtable](../../../core/libs/prx/libc/src/LocaleSupport.cpp) (libc, NID `Gtsl8PUl40U`) has eleven slots in the order of microsoft/STL's and Dinkumware's declarations; its size is not measured. The `do_*` functions read the facet at the offsets the `numpunct<wchar_t>` `_Getcat` entry records. The destructor slots release no strings, so a facet whose builder allocated them leaks them, and the offset-to-top and typeinfo slots are zero.
