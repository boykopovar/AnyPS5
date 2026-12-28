# libSceLibcInternal

## remove [_ZNKSt7codecvtIwc9_MbstatetE10do_unshiftERS0_PcS3_RS3_]

## remove [_ZNKSt7codecvtIwc9_MbstatetE5do_inERS0_PKcS4_RS4_PwS6_RS6_]

## remove [_ZNKSt7codecvtIwc9_MbstatetE6do_outERS0_PKwS4_RS4_PcS6_RS6_]

## remove [_ZNKSt7codecvtIwc9_MbstatetE9do_lengthERS0_PKcS4_m]

## add Functional

- [codecvt<wchar_t,char,_Mbstatet> conversion members](../../../core/libs/prx/libSceLibcInternal/CodecvtWide.cpp) (libSceLibcInternal, NIDs `WAPkmrXx2o8`, `ABFE75lbcDc`, `oDtGxrzLXMU` and `G1zcPUEvY7U`) were not compared with the console's `libSceLibcInternal.sprx` and no title was seen calling them. They follow the Microsoft STL [xlocale](https://github.com/microsoft/STL/blob/7581ffdf333eb8d85f5daf254687a0cc332f9336/stl/inc/xlocale) with `libc`'s `_Mbrtowc` and `_Wcrtomb` and 16-bit `wchar_t`: the conversion vector of the facet object is not read, so a facet built for a locale other than "C" converts as UTF-8 too, and `do_in` starts from a clean state and leaves the given one untouched, as `libc`'s `__sce_v2` facet does
