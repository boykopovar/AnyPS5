# libc

## change [std::__sce_v2 locale::global, empty, classic and _Locinfo by category]

- [std::__sce_v2 locale::global, empty, classic and _Locinfo by category](../../../core/libs/prx/libc/src/LocaleSupport.cpp) (libc) - measured from the `libc.prx` bundled with PPSA03671 (J03848509). `_Setgloballocale` registers no exit-time release of the global locale, and a null locale throws there. `global()` calls `setlocale` by the new locale's category mask; `setlocale` here keeps no state.
