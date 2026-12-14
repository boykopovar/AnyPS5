# libSceLibcInternal

## add Unknown function info

- [std::num_put<wchar_t>::_Iput](../../../core/libs/prx/libSceLibcInternal/WideNumPutField.cpp) (libSceLibcInternal) - console behavior for unreadable or read-only `ios_base`, unreadable locale/facet/vtable records, unreadable digit or grouping buffers, or non-executable `ctype`/`numpunct` vtable callbacks is unverified; invalid pointers and non-executable callbacks throw `std::invalid_argument` before emitting output while preserving `errno`, and hosts without a checked executable-address probe throw `std::runtime_error`.
