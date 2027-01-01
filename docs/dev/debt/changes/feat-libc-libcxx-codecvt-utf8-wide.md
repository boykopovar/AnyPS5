# libc

## add Functional

- [libc++ codecvt_utf8<wchar_t>](../../../core/libs/prx/libc/src/LibcxxCodecvtUtf8Wide.cpp) (libc) - the conversions of the plain `codecvt<wchar_t, char, mbstate_t>` base are not implemented and throw. Its destructor passes a named locale to `free`, as the PS5 payload SDK's `freelocale` does; the console modules export no `freelocale`, and a locale from another allocator is not measured. `__codecvt_utf8<wchar_t>` conversions and type info and the base constructor and destructor follow LLVM libc++ 17.0.6 (`locale.cpp`, `<codecvt>`) with the 16-bit guest `wchar_t` (UCS-2, so a surrogate or a four-byte sequence is an error), not a console module. The exports of a title's libc++ are not measured. An inaccessible object or range throws `std::invalid_argument`, where libc++ crashes. Closes when: a title's libc++ is compared
