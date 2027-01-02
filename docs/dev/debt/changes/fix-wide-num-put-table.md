# libc

## change [num_put<wchar_t> vtable]

- [num_put<wchar_t> vtable](../../../core/libs/prx/libc/src/LocaleSupport.cpp) (libc, NID `59oywaaZbJk`) is fourteen `uintptr_t` slots matching `st_size` 112 on the title `libc.prx` from PPSA16833 (offset-to-top, typeinfo, two destructors, `_Incref`/`_Decref`, and eight `do_put` virtuals). The console's wide `do_put` bodies were not read: slots 6 through 13 run the code of `num_put<char>::do_put` with the stream's `ctype<wchar_t>` and `numpunct<wchar_t>` facets and have its gaps. A stream locale without a `ctype<wchar_t>` facet zero-extends the digits. Offset-to-top and typeinfo stay zero, unlike the console's relocated entries.
