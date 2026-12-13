# libSceLibcInternal

## add Wide classification and translation

- [Wide classification and translation](../../../core/libs/prx/libSceLibcInternal/InventoryExports.cpp) (libSceLibcInternal) - firmware 13.40 exports `wctype` (NID `+3PtYiUxl-U`), `iswctype` (`45E7omS0vvc`), `wctrans` (`seyrqIc4ovc`) and `towctrans` (`BEKIcbCV-MU`), which this module does not implement. A payload process on a PS5 (firmware 13.40) linked against `libSceLibcInternal.sprx` got the enumerated class numbers from `wctype` (`alnum` 1 to `blank` 12), `wctrans("tolower")` 1 and `wctrans("toupper")` 2, and `iswctype` accepted them. It also reported `MB_CUR_MAX` 1, `iswprint` false for U+00E9 and U+65E5, and `btowc`/`wctob` only for ASCII. A title's bundled `libc.prx` returns the FreeBSD masks instead (see `libc.md`), so one implementation cannot serve both libraries.
