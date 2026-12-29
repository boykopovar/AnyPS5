# libc

## add Functional

- [libc++ codecvt_utf8<wchar_t>](../../../core/libs/prx/libc/src/LibcxxCodecvtUtf8Wide.cpp) (libc) - `__codecvt_utf8<wchar_t>` conversions and type info and the `codecvt<wchar_t, char, mbstate_t>` base constructor and destructor follow LLVM libc++ 17.0.6 (`locale.cpp`, `<codecvt>`) with the 16-bit guest `wchar_t` (UCS-2, so a surrogate or a four-byte sequence is an error), not a console module. The exports of a title's libc++ are not measured. The conversions of the plain `codecvt<wchar_t, char, mbstate_t>` base are not implemented and throw, as does destroying a facet that holds a named locale. An inaccessible object or range throws `std::invalid_argument`, where libc++ crashes.
