# libc

## add Functional

- [Classic libc++ ctype<wchar_t> and collate<wchar_t>](../../../core/libs/prx/libc/src/RuneLocale.cpp) (libc) - only the locale ids are exported; the facets are reached through `use_facet` on the classic locale and have no constructor, destructor or type info exports, so a guest cannot derive from them. They follow LLVM libc++ 17.0.6 (`locale.cpp`, `<__locale>`) with the 16-bit guest `wchar_t` and the 64-bit masks of `_DefaultRuneLocale`, not a console module: only characters below 0x80 have a class or a case. An unreadable or unwritable `ctype` range and direct deletion of a facet throw `std::invalid_argument`; `collate` ranges use the guest fault path, as `collate<char>` does.
